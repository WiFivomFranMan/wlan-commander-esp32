/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_web_server.h"

#if WLC_TARGET_S3

#include "wlc_web_assets.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_https_server.h>
#include <esp_random.h>
#include <lwip/sockets.h>
#include <mbedtls/ecp.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform.h>
#include <mbedtls/x509_crt.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

namespace wlc {

namespace {

WebApi* g_api = nullptr;
httpd_handle_t g_https = nullptr;
int g_plain = -1;          // listens on the web port and only answers "go to https"
int g_plain_client = -1;
uint64_t g_plain_since = 0;
std::string g_plain_head;
std::atomic<bool> g_push_queued{false};

struct OpenPage { int fd; uint32_t link; };
std::vector<OpenPage> g_pages;  // only touched in the task of the web server

int random_for_tls(void*, unsigned char* out, size_t n) {
  esp_fill_random(out, n);
  return 0;
}

void* big_calloc(size_t n, size_t size) {
  const size_t bytes = n * size;
  void* p = bytes >= 512 ? heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
  return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// ----- The certificate -----
bool make_certificate(const std::string& hostname, std::vector<uint8_t>& crt, std::vector<uint8_t>& key) {
  std::string name;
  for (char c : hostname) if (isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '.' || c == '_') name += c;
  if (name.empty()) name = "wlan-commander-console";
  const std::string dn = "CN=" + name + ",O=WLAN Commander console", local = name + ".local";
  mbedtls_pk_context pk;
  mbedtls_x509write_cert w;
  mbedtls_pk_init(&pk);
  mbedtls_x509write_crt_init(&w);
  std::vector<uint8_t> buf(2048);
  int r = mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
  if (!r) r = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), random_for_tls, nullptr);
  mbedtls_x509write_crt_set_subject_key(&w, &pk);
  mbedtls_x509write_crt_set_issuer_key(&w, &pk);
  mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
  if (!r) r = mbedtls_x509write_crt_set_subject_name(&w, dn.c_str());
  if (!r) r = mbedtls_x509write_crt_set_issuer_name(&w, dn.c_str());
  unsigned char serial[8];
  random_for_tls(nullptr, serial, sizeof(serial));
  serial[0] = (serial[0] & 0x7F) | 0x40;
  if (!r) r = mbedtls_x509write_crt_set_serial_raw(&w, serial, sizeof(serial));
  if (!r) r = mbedtls_x509write_crt_set_validity(&w, "20260101000000", "20360101000000");  // the board has no clock
  if (!r) r = mbedtls_x509write_crt_set_basic_constraints(&w, 0, -1);
  if (!r) {
    static const uint8_t usb_ip[4] = {198, 18, 42, 1}, hotspot_ip[4] = {192, 168, 4, 1};
    mbedtls_x509_san_list san[4]{};
    for (int i = 0; i < 4; i++) san[i].next = i < 3 ? &san[i + 1] : nullptr;
    const std::string* names[2] = {&name, &local};
    for (int i = 0; i < 2; i++) {
      san[i].node.type = MBEDTLS_X509_SAN_DNS_NAME;
      san[i].node.san.unstructured_name.p = reinterpret_cast<uint8_t*>(const_cast<char*>(names[i]->data()));
      san[i].node.san.unstructured_name.len = names[i]->size();
      san[i + 2].node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
      san[i + 2].node.san.unstructured_name.p = const_cast<uint8_t*>(i ? hotspot_ip : usb_ip);
      san[i + 2].node.san.unstructured_name.len = 4;
    }
    r = mbedtls_x509write_crt_set_subject_alternative_name(&w, san);
  }
  if (!r) {
    r = mbedtls_x509write_crt_der(&w, buf.data(), buf.size(), random_for_tls, nullptr);
    if (r > 0) crt.assign(buf.end() - r, buf.end());
    r = r > 0 ? 0 : -1;
  }
  if (!r) {
    r = mbedtls_pk_write_key_der(&pk, buf.data(), buf.size());
    if (r > 0) key.assign(buf.end() - r, buf.end());
    r = r > 0 ? 0 : -1;
  }
  secure_zero(buf.data(), buf.size());
  mbedtls_x509write_crt_free(&w);
  mbedtls_pk_free(&pk);
  return r == 0;
}

bool certificate(ConfigStore* cfg, std::vector<uint8_t>& crt, std::vector<uint8_t>& key) {
  std::string crt_text, key_text;
  bool ok = cfg->load_tls_identity(crt_text, key_text) && base64_decode(crt_text, crt) && base64_decode(key_text, key);
  if (ok) {  // both parts must belong together, or no browser gets in
    mbedtls_x509_crt c;
    mbedtls_pk_context k;
    mbedtls_x509_crt_init(&c);
    mbedtls_pk_init(&k);
    ok = mbedtls_x509_crt_parse_der(&c, crt.data(), crt.size()) == 0 &&
         mbedtls_pk_parse_key(&k, key.data(), key.size(), nullptr, 0, random_for_tls, nullptr) == 0 &&
         mbedtls_pk_check_pair(&c.pk, &k, random_for_tls, nullptr) == 0;
    mbedtls_x509_crt_free(&c);
    mbedtls_pk_free(&k);
  }
  if (!ok) {
    ok = make_certificate(cfg->active().hostname, crt, key);
    if (ok) {
      key_text = base64_encode(key.data(), key.size());
      cfg->save_tls_identity(base64_encode(crt.data(), crt.size()), key_text);
    }
  }
  if (!key_text.empty()) secure_zero(&key_text[0], key_text.size());
  return ok;
}

// ----- Requests -----
std::string header(httpd_req_t* q, const char* name) {
  const size_t n = httpd_req_get_hdr_value_len(q, name);
  if (!n || n > 1024) return "";
  std::string v(n + 1, '\0');
  if (httpd_req_get_hdr_value_str(q, name, &v[0], v.size()) != ESP_OK) return "";
  v.resize(n);
  return v;
}

WebRequest read_request(httpd_req_t* q) {
  WebRequest r;
  r.post = q->method == HTTP_POST;
  const std::string uri = q->uri;
  const size_t mark = uri.find('?');
  r.path = uri.substr(0, mark);
  if (mark != std::string::npos) r.query = uri.substr(mark + 1);
  r.cookie = header(q, "Cookie");
  r.csrf = header(q, "X-WLC-CSRF");
  r.origin = header(q, "Origin");
  r.host = header(q, "Host");
  sockaddr_storage a{};
  socklen_t len = sizeof(a);
  if (getpeername(httpd_req_to_sockfd(q), reinterpret_cast<sockaddr*>(&a), &len) == 0) {
    char text[48] = "";
    if (a.ss_family == AF_INET) inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&a)->sin_addr, text, sizeof(text));
    else inet_ntop(AF_INET6, &reinterpret_cast<sockaddr_in6*>(&a)->sin6_addr, text, sizeof(text));
    r.peer = text;
  }
  return r;
}

const char* status_line(int status) {
  switch (status) {
    case 200: return "200 OK";
    case 400: return "400 Bad Request";
    case 401: return "401 Unauthorized";
    case 403: return "403 Forbidden";
    case 413: return "413 Content Too Large";
    case 429: return "429 Too Many Requests";
    case 503: return "503 Service Unavailable";
    default: return "404 Not Found";
  }
}

esp_err_t send_file(httpd_req_t* q, const char* type, const uint8_t* data, size_t len, bool page) {
  httpd_resp_set_type(q, type);
  httpd_resp_set_hdr(q, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(q, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(q, "Cache-Control", page ? "no-store" : "private, max-age=604800");
  if (page) {
    httpd_resp_set_hdr(q, "Content-Security-Policy", kWebPagePolicy);
    httpd_resp_set_hdr(q, "Referrer-Policy", "no-referrer");
  }
  return httpd_resp_send(q, reinterpret_cast<const char*>(data), len);
}

esp_err_t on_request(httpd_req_t* q) {
  WebRequest r = read_request(q);
  if (!r.post) {
    if (r.path == "/") return send_file(q, "text/html; charset=utf-8", kWebPage, sizeof(kWebPage), true);
    if (r.path == "/x.js") return send_file(q, "text/javascript", kWebTerminal, sizeof(kWebTerminal), false);
    if (r.path == "/f.js") return send_file(q, "text/javascript", kWebFit, sizeof(kWebFit), false);
    if (r.path == "/x.css") return send_file(q, "text/css", kWebStyle, sizeof(kWebStyle), false);
  } else if (q->content_len > WebApi::kMaxBody) {
    httpd_resp_set_status(q, status_line(413));
    httpd_resp_send(q, "{\"ok\":false,\"error\":\"too_long\"}", HTTPD_RESP_USE_STRLEN);
    return ESP_FAIL;  // closes: the rest of the body is not read
  } else {
    r.body.resize(q->content_len);
    for (size_t got = 0; got < r.body.size();) {
      const int n = httpd_req_recv(q, &r.body[got], r.body.size() - got);
      if (n <= 0) return ESP_FAIL;
      got += n;
    }
  }
  const WebReply a = g_api->handle(r, monotonic_ms());
  if (!r.body.empty()) secure_zero(&r.body[0], r.body.size());  // may hold a password
  httpd_resp_set_status(q, status_line(a.status));
  httpd_resp_set_type(q, a.type.c_str());
  httpd_resp_set_hdr(q, "Cache-Control", "no-store");
  if (!a.set_cookie.empty()) httpd_resp_set_hdr(q, "Set-Cookie", a.set_cookie.c_str());
  return httpd_resp_send(q, a.body.data(), a.body.size());
}

// ----- Text to open pages -----
uint32_t link_of(int fd) {
  for (const OpenPage& p : g_pages) if (p.fd == fd) return p.link;
  return 0;
}

void forget_page(int fd) {
  if (const uint32_t link = link_of(fd)) g_api->close_link(link);
  g_pages.erase(std::remove_if(g_pages.begin(), g_pages.end(), [&](const OpenPage& p) { return p.fd == fd; }), g_pages.end());
}

void on_close(httpd_handle_t, int fd) {
  forget_page(fd);
  close(fd);
}

esp_err_t on_socket(httpd_req_t* q) {
  uint8_t buf[600];
  httpd_ws_frame_t f{};
  esp_err_t e = httpd_ws_recv_frame(q, &f, 0);
  if (e != ESP_OK || f.len > sizeof(buf)) return ESP_FAIL;
  f.payload = buf;
  if (f.len && (e = httpd_ws_recv_frame(q, &f, sizeof(buf))) != ESP_OK) return e;
  // The server says nothing of a new WebSocket before its first text. That one must be the page's key.
  const int fd = httpd_req_to_sockfd(q);
  if (f.type == HTTPD_WS_TYPE_TEXT) {
    const uint32_t link = link_of(fd) ? 0 : g_api->attach_link(std::string(reinterpret_cast<char*>(buf), f.len), monotonic_ms());
    if (!link) return ESP_FAIL;
    g_pages.push_back({fd, link});
  } else if (f.type == HTTPD_WS_TYPE_BINARY) {
    g_api->link_input(link_of(fd), buf, f.len, monotonic_ms());
  }
  return ESP_OK;
}

void push_text(void*) {
  g_push_queued = false;
  const std::vector<OpenPage> pages = g_pages;
  for (const OpenPage& p : pages) {
    if (!g_api->link_alive(p.link, monotonic_ms())) {
      httpd_sess_trigger_close(g_https, p.fd);
      continue;
    }
    httpd_sess_update_lru_counter(g_https, p.fd);  // an open page is not the one to close for a new visitor
    const std::string out = g_api->link_output(p.link, 8192);
    if (out.empty()) continue;
    httpd_ws_frame_t f{};
    f.type = HTTPD_WS_TYPE_BINARY;
    f.payload = reinterpret_cast<uint8_t*>(const_cast<char*>(out.data()));
    f.len = out.size();
    if (httpd_ws_send_frame_async(g_https, p.fd, &f) != ESP_OK) httpd_sess_trigger_close(g_https, p.fd);
  }
}

// ----- Port 80: the way to the encrypted page -----
void plain_close_client() {
  if (g_plain_client >= 0) close(g_plain_client);
  g_plain_client = -1;
  g_plain_head.clear();
}

void plain_start(uint16_t port) {
  g_plain = socket(AF_INET, SOCK_STREAM, 0);
  if (g_plain < 0) return;
  const int yes = 1;
  setsockopt(g_plain, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  if (bind(g_plain, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(g_plain, 2) != 0) {
    close(g_plain);
    g_plain = -1;
    return;
  }
  fcntl(g_plain, F_SETFL, O_NONBLOCK);
}

void plain_poll(uint64_t now_ms) {
  if (g_plain < 0) return;
  if (g_plain_client < 0) {
    g_plain_client = accept(g_plain, nullptr, nullptr);
    if (g_plain_client < 0) return;
    fcntl(g_plain_client, F_SETFL, O_NONBLOCK);
    g_plain_since = now_ms;
  }
  char buf[256];
  const int n = recv(g_plain_client, buf, sizeof(buf), 0);
  if (n > 0) g_plain_head.append(buf, n);
  const bool whole = g_plain_head.find("\r\n\r\n") != std::string::npos || g_plain_head.size() >= 2048;
  if (!whole) {
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) || now_ms - g_plain_since > 2000) plain_close_client();
    return;
  }
  sockaddr_in me{};
  socklen_t len = sizeof(me);
  char ip[16] = "";
  getsockname(g_plain_client, reinterpret_cast<sockaddr*>(&me), &len);
  inet_ntop(AF_INET, &me.sin_addr, ip, sizeof(ip));
  // Not permanent: a browser must not remember it for another board that has this address later.
  const std::string answer = "HTTP/1.1 302 Found\r\nLocation: " + https_location(g_plain_head, ip) +
                             "\r\nContent-Length: 0\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
  send(g_plain_client, answer.data(), answer.size(), 0);
  plain_close_client();
}

}  // namespace

void web_server_use_psram() { mbedtls_platform_set_calloc_free(big_calloc, heap_caps_free); }

void web_server_start(WebApi* api, ConfigStore* cfg) {
  if (g_https || !api || !cfg) return;
  g_api = api;
  std::vector<uint8_t> crt, key;
  if (!certificate(cfg, crt, key)) {
    Serial.println("WLC_WEB no certificate, the web page stays off");
    return;
  }
  uint8_t digest[32];
  sha256(crt.data(), crt.size(), digest);
  api->set_certificate(hex_encode(digest, sizeof(digest)));

  httpd_ssl_config_t c = HTTPD_SSL_CONFIG_DEFAULT();
  c.servercert = crt.data();  // copied by the start
  c.servercert_len = crt.size();
  c.prvtkey_pem = key.data();
  c.prvtkey_len = key.size();
  c.httpd.stack_size = 8192;  // measured: 5.9 KB
  c.httpd.max_open_sockets = 4;
  c.httpd.uri_match_fn = httpd_uri_match_wildcard;
  c.httpd.close_fn = on_close;
  c.httpd.keep_alive_enable = true;  // notices a page whose phone went away
  c.httpd.keep_alive_idle = 20;
  c.httpd.keep_alive_interval = 5;
  c.httpd.keep_alive_count = 3;
  const esp_err_t e = httpd_ssl_start(&g_https, &c);
  secure_zero(key.data(), key.size());
  if (e != ESP_OK) {
    Serial.printf("WLC_WEB did not start: %s\n", esp_err_to_name(e));
    g_https = nullptr;
    return;
  }
  httpd_uri_t u{};
  u.uri = "/ws";
  u.method = HTTP_GET;
  u.handler = on_socket;
  u.is_websocket = true;
  httpd_register_uri_handler(g_https, &u);
  for (const httpd_method_t m : {HTTP_GET, HTTP_POST}) {
    httpd_uri_t all{};
    all.uri = "/*";
    all.method = m;
    all.handler = on_request;
    httpd_register_uri_handler(g_https, &all);
  }
  const uint16_t plain = cfg->active().web_port;
  if (plain != 443) plain_start(plain);
}

void web_server_stop() {
  plain_close_client();
  if (g_plain >= 0) close(g_plain);
  g_plain = -1;
  if (!g_https) return;
  httpd_ssl_stop(g_https);
  g_https = nullptr;
  g_pages.clear();
  g_push_queued = false;
  if (g_api) g_api->sign_everybody_out();
}

bool web_server_running() { return g_https != nullptr; }

void web_server_poll(uint64_t now_ms) {
  if (!g_https) return;
  plain_poll(now_ms);
  static uint64_t last_look = 0;
  const bool look = now_ms - last_look >= 2000;  // also closes pages that were signed out elsewhere
  if ((look || g_api->output_waiting()) && !g_push_queued.exchange(true)) {
    last_look = now_ms;
    if (httpd_queue_work(g_https, push_text, nullptr) != ESP_OK) g_push_queued = false;
  }
}

}  // namespace wlc

#elif !WLC_TARGET_HOST  // The C5's program memory is too small for the encrypted page, and there is no other.

namespace wlc {
void web_server_use_psram() {}
void web_server_start(WebApi*, ConfigStore*) {}
void web_server_stop() {}
bool web_server_running() { return false; }
void web_server_poll(uint64_t) {}
}  // namespace wlc

#endif
