/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_serial_mux.h"

#include <algorithm>
#include <cstring>

#if !WLC_TARGET_HOST
  #include <Arduino.h>
  #include <driver/uart.h>
  #include <freertos/FreeRTOS.h>
  #include <freertos/task.h>
#endif

namespace wlc {

const std::vector<uint32_t>& AutoBaudScorer::candidate_rates() {
  static const std::vector<uint32_t> kRates = {
    9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600
  };
  return kRates;
}

void AutoBaudScorer::reset() {
  scores_.clear();
  sample_counts_.clear();
}

int AutoBaudScorer::score_buffer(const uint8_t* data, size_t len, uint32_t framing_errors) const {
  if (!data || len == 0) return 0;
  int score = 0;
  size_t printable = 0;
  size_t crlf = 0;
  size_t garbage = 0;
  for (size_t i = 0; i < len; ++i) {
    uint8_t b = data[i];
    if ((b >= 0x20 && b <= 0x7E) || b == '\t') {
      ++printable;
      score += 2;
    } else if (b == '\r' || b == '\n' || b == 0x1B || b == 0x08) {
      ++crlf;
      score += 3;
    } else {
      ++garbage;
      score -= 6;
    }
  }
  if (framing_errors > 0) {
    score -= static_cast<int>(framing_errors * 25);
  }
  if (len >= 4 && (printable + crlf) * 100 / len >= 85 && framing_errors == 0) {
    score += 20;
  }
  (void)garbage;
  return score;
}

void AutoBaudScorer::observe(uint32_t current_baud, const uint8_t* data, size_t len, uint32_t framing_errors) {
  int s = score_buffer(data, len, framing_errors);
  scores_[current_baud] += s;
  sample_counts_[current_baud] += len;
}

uint32_t AutoBaudScorer::best_baud(uint32_t fallback_baud) const {
  if (scores_.empty()) return fallback_baud;
  uint32_t best = fallback_baud;
  int64_t best_score = -1000000000LL;
  for (const auto& kv : scores_) {
    if (kv.second > best_score) {
      best_score = kv.second;
      best = kv.first;
    }
  }
  return best;
}

SerialMux::SerialMux(FlightRecorder* flight_log) : flight_log_(flight_log) {}

SerialMux::PortSlot* SerialMux::find_port(const std::string& path) {
  auto it = ports_.find(path);
  return it == ports_.end() || it->second.leaving ? nullptr : &it->second;
}

const SerialMux::PortSlot* SerialMux::find_port(const std::string& path) const {
  auto it = ports_.find(path);
  return it == ports_.end() || it->second.leaving ? nullptr : &it->second;
}

WlcSerialPortBackend* SerialMux::use_port(const std::string& path, uint16_t* paste_guard_ms) {
  std::lock_guard<std::mutex> lk(mu_);
  PortSlot* p = find_port(path);
  if (!p || !p->backend) return nullptr;
  if (paste_guard_ms) *paste_guard_ms = p->info.paste_guard_ms;
  p->users++;
  return p->backend;
}

void SerialMux::end_use(const std::string& path) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = ports_.find(path);  // still there: unregister_port() waits for this
  if (it != ports_.end() && --it->second.users == 0) port_free_.notify_all();
}

void SerialMux::apply_config_defaults(const DeviceConfig& cfg) {
  for (const auto& kv : cfg.ports) {
    const PortDefaults& pd = kv.second;
    set_port_params(kv.first, pd.baud, pd.data_bits, pd.parity, pd.stop_bits, pd.hw_flow, pd.autobaud, pd.paste_guard_ms);
  }
}

bool SerialMux::register_port(const SerialPortInfo& info, WlcSerialPortBackend* backend) {
  if (info.path.empty()) return false;
  std::lock_guard<std::mutex> lk(mu_);
  PortSlot slot;
  slot.info = info;
  slot.backend = backend;
  if (backend) slot.info.online = backend->is_online();
  auto it = ports_.find(info.path);
  if (it != ports_.end()) {
    if (it->second.leaving) return false;
    slot.users = it->second.users;
  }
  ports_[info.path] = std::move(slot);
  return true;
}

void SerialMux::unregister_port(const std::string& path) {
  std::unique_lock<std::mutex> lk(mu_);
  auto it = ports_.find(path);
  if (it == ports_.end()) return;
  it->second.leaving = true;
  port_free_.wait(lk, [&]() { return it->second.users == 0; });
  ports_.erase(it);
}

bool SerialMux::has_port(const std::string& path) const {
  std::lock_guard<std::mutex> lk(mu_);
  return find_port(path) != nullptr;
}

std::vector<SerialPortInfo> SerialMux::list_ports() const {
  std::lock_guard<std::mutex> lk(mu_);
  std::vector<SerialPortInfo> out;
  out.reserve(ports_.size());
  for (const auto& kv : ports_) {
    if (kv.second.leaving) continue;
    SerialPortInfo info = kv.second.info;
    if (kv.second.backend) info.online = kv.second.backend->is_online();
    out.push_back(std::move(info));
  }
  return out;
}

bool SerialMux::get_port_info(const std::string& path, SerialPortInfo& out) const {
  std::lock_guard<std::mutex> lk(mu_);
  const PortSlot* p = find_port(path);
  if (!p) return false;
  out = p->info;
  if (p->backend) out.online = p->backend->is_online();
  return true;
}

bool SerialMux::set_port_params(const std::string& path, uint32_t baud, uint8_t data_bits,
                                char parity, uint8_t stop_bits, bool hw_flow,
                                bool autobaud, uint16_t paste_guard_ms) {
  // A USB cable answers in the task that also delivers received text, and that one needs mu_: so mu_
  // is not held while the backend works.
  std::lock_guard<std::mutex> one_at_a_time(params_mu_);
  WlcSerialPortBackend* backend = use_port(path);
  if (backend) {
    const bool ok = backend->set_params(baud, data_bits, parity, stop_bits, hw_flow);
    end_use(path);
    if (!ok) return false;
  }
  std::lock_guard<std::mutex> lk(mu_);
  PortSlot* p = find_port(path);
  if (!p) return false;
  p->info.baud = baud;
  p->info.data_bits = data_bits;
  p->info.parity = parity;
  p->info.stop_bits = stop_bits;
  p->info.hw_flow = hw_flow;
  p->info.autobaud = autobaud;
  p->info.paste_guard_ms = paste_guard_ms;
  return true;
}

size_t SerialMux::write_to_port(const std::string& path, const uint8_t* data, size_t len) {
  if (!data || len == 0) return 0;
  uint16_t paste_guard_ms = 0;
  WlcSerialPortBackend* backend = use_port(path, &paste_guard_ms);
  if (!backend) return 0;

  size_t total_written = 0;
  if (paste_guard_ms == 0 || len <= 1) {
    total_written = backend->write_bytes(data, len);
  } else {
    // Pace after newlines to protect slow router/switch bootloaders
    size_t start = 0;
    for (size_t i = 0; i < len; ++i) {
      if (data[i] == '\n' || data[i] == '\r' || i + 1 == len) {
        size_t chunk_len = i - start + 1;
        total_written += backend->write_bytes(data + start, chunk_len);
        if ((data[i] == '\n' || data[i] == '\r') && i + 1 < len) {
#if !WLC_TARGET_HOST
          vTaskDelay(pdMS_TO_TICKS(paste_guard_ms));
#endif
        }
        start = i + 1;
      }
    }
  }

  {
    std::lock_guard<std::mutex> lk(mu_);
    if (PortSlot* p = find_port(path)) p->info.tx_bytes += total_written;
  }
  end_use(path);
  return total_written;
}

bool SerialMux::send_break(const std::string& path, uint32_t duration_ms) {
  if (duration_ms < 50) duration_ms = 50;
  if (duration_ms > 3000) duration_ms = 3000;
  WlcSerialPortBackend* backend = use_port(path);
  if (!backend) return false;
  const bool ok = backend->send_break(duration_ms);
  if (ok) {
    std::lock_guard<std::mutex> lk(mu_);
    if (PortSlot* p = find_port(path)) p->info.break_count += 1;
  }
  end_use(path);
  return ok;
}

void SerialMux::ingest_rx(const std::string& path, const uint8_t* data, size_t len, uint32_t framing_errors) {
  if (!data || len == 0) return;
  std::vector<std::shared_ptr<RxListener>> to_call;
  {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = ports_.find(path);
    if (it != ports_.end()) {
      it->second.info.rx_bytes += len;
      it->second.autobaud_scorer.observe(it->second.info.baud, data, len, framing_errors);
      it->second.info.suggested_baud = it->second.autobaud_scorer.best_baud(it->second.info.baud);
    }
    to_call.reserve(listeners_.size());
    for (const auto& kv : listeners_) to_call.push_back(kv.second);
  }

  if (flight_log_) {
    flight_log_->record(path, data, len, monotonic_ms());
  }
  for (const auto& l : to_call) {
    {
      std::lock_guard<std::mutex> lk(l->mu);
      if (l->removed) continue;
      l->running++;
    }
    if (l->cb) l->cb(path, data, len);
    std::lock_guard<std::mutex> lk(l->mu);
    if (--l->running == 0) l->ended.notify_all();
  }
}

void SerialMux::record_rx_drop(const std::string& path, size_t dropped_bytes) {
  if (dropped_bytes == 0) return;
  std::lock_guard<std::mutex> lk(mu_);
  auto it = ports_.find(path);
  if (it != ports_.end()) {
    it->second.info.rx_dropped_bytes += dropped_bytes;
  }
}

void SerialMux::poll_all() {
  std::vector<std::string> paths;
  {
    std::lock_guard<std::mutex> lk(mu_);
    paths.reserve(ports_.size());
    for (const auto& kv : ports_) {
      if (!kv.second.leaving && kv.second.backend && kv.second.backend->is_online()) paths.push_back(kv.first);
    }
  }
  uint8_t buf[512];
  for (const std::string& path : paths) {
    WlcSerialPortBackend* backend = use_port(path);
    if (!backend) continue;
    // Catch up after a slow pass, but leave the other ports and tasks their turn.
    for (int i = 0; i < 8; i++) {
      uint32_t ferr = 0;
      const size_t got = backend->poll_rx(buf, sizeof(buf), &ferr);
      if (got > 0) ingest_rx(path, buf, got, ferr);
      if (got < sizeof(buf)) break;
    }
    end_use(path);
  }
}

int SerialMux::add_rx_listener(SerialRxCallback cb) {
  auto l = std::make_shared<RxListener>(std::move(cb));
  std::lock_guard<std::mutex> lk(mu_);
  int id = next_listener_id_++;
  listeners_[id] = std::move(l);
  return id;
}

void SerialMux::remove_rx_listener(int id) {
  std::shared_ptr<RxListener> l;
  {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = listeners_.find(id);
    if (it == listeners_.end()) return;
    l = std::move(it->second);
    listeners_.erase(it);
  }
  std::unique_lock<std::mutex> lk(l->mu);
  l->removed = true;
  l->ended.wait(lk, [&]() { return l->running == 0; });
}

size_t SerialMux::online_port_count() const {
  std::lock_guard<std::mutex> lk(mu_);
  size_t count = 0;
  for (const auto& kv : ports_) {
    bool up = kv.second.backend ? kv.second.backend->is_online() : kv.second.info.online;
    if (up) ++count;
  }
  return count;
}

std::string SerialMux::resolve_port_or_default(const std::string& requested, const std::string& default_port) const {
  std::lock_guard<std::mutex> lk(mu_);
  if (!requested.empty() && find_port(requested)) {
    return requested;
  }
  if (!default_port.empty() && find_port(default_port)) {
    return default_port;
  }
  for (const auto& kv : ports_) if (!kv.second.leaving) return kv.first;
  return default_port;
}

#if !WLC_TARGET_HOST
EspUartBackend::EspUartBackend(int uart_num, int tx_pin, int rx_pin, int rts_pin, int cts_pin)
    : uart_num_(uart_num), tx_pin_(tx_pin), rx_pin_(rx_pin), rts_pin_(rts_pin), cts_pin_(cts_pin) {}

EspUartBackend::~EspUartBackend() {
  end();
}

bool EspUartBackend::begin(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) {
  if (tx_pin_ < 0 || rx_pin_ < 0) return false;
  if (started_) end();

  uart_config_t cfg{};
  cfg.baud_rate = static_cast<int>(baud);
  cfg.data_bits = (data_bits == 7) ? UART_DATA_7_BITS :
                  (data_bits == 6) ? UART_DATA_6_BITS :
                  (data_bits == 5) ? UART_DATA_5_BITS : UART_DATA_8_BITS;
  cfg.parity = (parity == 'E') ? UART_PARITY_EVEN :
               (parity == 'O') ? UART_PARITY_ODD : UART_PARITY_DISABLE;
  cfg.stop_bits = (stop_bits == 2) ? UART_STOP_BITS_2 : UART_STOP_BITS_1;
  bool use_flow = hw_flow && (rts_pin_ >= 0) && (cts_pin_ >= 0);
  cfg.flow_ctrl = use_flow ? UART_HW_FLOWCTRL_CTS_RTS : UART_HW_FLOWCTRL_DISABLE;
  cfg.rx_flow_ctrl_thresh = 122;
  cfg.source_clk = UART_SCLK_DEFAULT;

  if (uart_driver_install(static_cast<uart_port_t>(uart_num_), kUartRxBufferBytes, 1024, 0, nullptr, 0) != ESP_OK) {
    return false;
  }
  if (uart_param_config(static_cast<uart_port_t>(uart_num_), &cfg) != ESP_OK ||
      uart_set_pin(static_cast<uart_port_t>(uart_num_),
                   tx_pin_, rx_pin_,
                   use_flow ? rts_pin_ : UART_PIN_NO_CHANGE,
                   use_flow ? cts_pin_ : UART_PIN_NO_CHANGE) != ESP_OK) {
    uart_driver_delete(static_cast<uart_port_t>(uart_num_));
    return false;
  }
  current_baud_ = baud;
  started_ = true;
  return true;
}

void EspUartBackend::end() {
  if (!started_) return;
  uart_driver_delete(static_cast<uart_port_t>(uart_num_));
  started_ = false;
}

bool EspUartBackend::set_params(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) {
  if (!started_) {
    return begin(baud, data_bits, parity, stop_bits, hw_flow);
  }
  uart_word_length_t wl = (data_bits == 7) ? UART_DATA_7_BITS :
                          (data_bits == 6) ? UART_DATA_6_BITS :
                          (data_bits == 5) ? UART_DATA_5_BITS : UART_DATA_8_BITS;
  uart_parity_t par = (parity == 'E') ? UART_PARITY_EVEN :
                      (parity == 'O') ? UART_PARITY_ODD : UART_PARITY_DISABLE;
  uart_stop_bits_t sb = (stop_bits == 2) ? UART_STOP_BITS_2 : UART_STOP_BITS_1;
  bool use_flow = hw_flow && (rts_pin_ >= 0) && (cts_pin_ >= 0);

  if (uart_set_baudrate(static_cast<uart_port_t>(uart_num_), baud) != ESP_OK) return false;
  if (uart_set_word_length(static_cast<uart_port_t>(uart_num_), wl) != ESP_OK) return false;
  if (uart_set_parity(static_cast<uart_port_t>(uart_num_), par) != ESP_OK) return false;
  if (uart_set_stop_bits(static_cast<uart_port_t>(uart_num_), sb) != ESP_OK) return false;
  if (uart_set_hw_flow_ctrl(static_cast<uart_port_t>(uart_num_),
                            use_flow ? UART_HW_FLOWCTRL_CTS_RTS : UART_HW_FLOWCTRL_DISABLE, 122) != ESP_OK) {
    return false;
  }
  current_baud_ = baud;
  return true;
}

size_t EspUartBackend::write_bytes(const uint8_t* data, size_t len) {
  if (!started_ || !data || len == 0) return 0;
  int w = uart_write_bytes(static_cast<uart_port_t>(uart_num_), reinterpret_cast<const char*>(data), len);
  return (w > 0) ? static_cast<size_t>(w) : 0;
}

bool EspUartBackend::send_break(uint32_t duration_ms) {
  if (!started_) return false;
  uint64_t bit_times = (static_cast<uint64_t>(current_baud_) * duration_ms) / 1000ULL;
  if (bit_times >= 1 && bit_times <= 250) {
    uint8_t dummy = 0;
    uart_write_bytes_with_break(static_cast<uart_port_t>(uart_num_), &dummy, 0, static_cast<int>(bit_times));
    uart_wait_tx_done(static_cast<uart_port_t>(uart_num_), pdMS_TO_TICKS(duration_ms + 50));
    return true;
  }
  // Long break (e.g. 250ms @ 9600 baud = 2400 bits): flush TX, invert TXD line (space hold), delay, restore
  uart_wait_tx_done(static_cast<uart_port_t>(uart_num_), pdMS_TO_TICKS(200));
  uart_set_line_inverse(static_cast<uart_port_t>(uart_num_), UART_SIGNAL_TXD_INV);
  vTaskDelay(pdMS_TO_TICKS(duration_ms));
  uart_set_line_inverse(static_cast<uart_port_t>(uart_num_), UART_SIGNAL_INV_DISABLE);
  return true;
}

size_t EspUartBackend::poll_rx(uint8_t* out, size_t max_len, uint32_t* framing_errors_out) {
  if (framing_errors_out) *framing_errors_out = 0;
  if (!started_ || !out || max_len == 0) return 0;
  size_t avail = 0;
  if (uart_get_buffered_data_len(static_cast<uart_port_t>(uart_num_), &avail) != ESP_OK || avail == 0) {
    return 0;
  }
  size_t to_read = std::min(avail, max_len);
  int got = uart_read_bytes(static_cast<uart_port_t>(uart_num_), out, to_read, 0);
  return (got > 0) ? static_cast<size_t>(got) : 0;
}
#endif

}  // namespace wlc
